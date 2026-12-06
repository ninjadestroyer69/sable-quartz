# TASK_004_TOOLCHAIN_REPORT

## Scope
Task 004 Phase 1 toolchain discovery (no large toolchain installs performed). Existing Termux ELF preserved.

## Environment (VERIFIED)
- Repo: `/data/data/com.termux/files/home/src/Open-rFactor-main`
- Backup created before this task: `~/src/Open-rFactor-main.pre_task004_20261206-082318` (156M)
- Host: ARM64 Termux (`aarch64`)
- Disk: `/dev/block/dm-77 223G total, 100G used, 123G avail (46%)`
- Network: `https://dl.google.com` reachable, `https://developer.android.com` reachable (HEAD check)

## Toolchain inventory (VERIFIED)

| Tool | Status | Evidence |
|---|---|---|
| CMake | installed | `cmake version 4.5.1` |
| Ninja | installed | `1.13.2` |
| pkg-config | installed | `0.29.2` |
| Clang/LLVM | installed (from prior task) | `clang 21.1.8` / Termux native |
| SDL3 | installed | `pkg-config sdl3` => `3.4.22` |
| zlib | installed | `1.4` |
| Java/JDK (`java`,`javac`) | missing | command not found |
| Gradle | missing | command not found |
| Android SDK cmdline-tools (`sdkmanager`) | missing | command not found |
| Google Android NDK (`ndk-build`) | missing | command not found |
| AAPT2 | missing (package available in repo) | `aapt2` not installed; pkg shows `aapt2 16.0.0.4-4` |
| apksigner | missing (package available in repo) | `apksigner` not installed; pkg shows `37.0.0` |
| zipalign | missing | command not found |
| adb/android-tools | missing (package available in repo) | `android-tools` not installed; pkg shows `37.0.0p1-3` |
| Android build-tools dir | missing | no `android-sdk/build-tools` |

## Install candidates (Termux packages, VERIFIED by pkg)
- `openjdk-17` (17.0.21.1) download ~96.3MB, installed ~223MB
- `gradle` (1:9.9.3) download ~133MB, installed ~154MB
- `aapt2` download ~0.96MB, installed ~3.6MB
- `apksigner` download ~1.07MB, installed ~1.2MB
- `android-tools` download ~2.38MB, installed ~17.1MB

## Official Android SDK/NDK feasibility (BLOCKING)
- Official Google Android NDK downloads are for host OS binaries (Linux x86_64 etc.). This device is Termux **aarch64**; NDK tool binaries cannot be executed natively here. (VERIFIED by device arch; no official aarch64-linux NDK host package found.)
- Full official SDK+NDK+Gradle Android app build on-device is therefore not feasible with official NDK binaries in this Termux environment.
- Termux native compiler can produce ARM64 ELF/shared objects, but that is **not** the same as an official Android NDK/Gradle APK toolchain.

## Decision
- Did not install JDK/Gradle/aapt2/apksigner because APK packaging still blocked by missing official NDK/SDK project integration and no verified SDL3 Android Java glue in repo. Installing them would consume space/time without producing a genuine APK in this session.
- Proceeded with highest-value verified milestone: build a real ARM64 Android-targeted shared object (`libOpen-rFactor.so`) using NDK API-level target and verified ELF/AArch64 checks, while clearly documenting it is **not** an installable APK.

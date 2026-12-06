# TASK_005_PIPELINE_REPORT

## Goal
Select a reliable pipeline for an official-Android-NDK-compatible ARM64 build/APK path, without faking results.

## Options evaluated

### A. Android ARM64 Termux local build (this tablet)
- Compatibility: **YES for native ELF / Termux-linked .so** (verified: clang/cmake/ninja/SDL3/zlib work; Task 003 ELF and Task 004 .so built).
- Official Android SDK/NDK: **NO**. No `sdkmanager/ndk-build/java/gradle/aapt2/apksigner` installed. Termux has `ndk-sysroot` but not official NDK host toolchain.
- Install reqs: openjdk-17 (~96MB dl/223MB), gradle (~133MB/154MB), aapt2/apksigner/android-tools small; but official NDK host binaries still missing.
- Storage/network: 122GB avail, network reachable to dl.google.com/developer.android.com.
- Can produce genuine Android APK: **NO (blocked)**. Can produce Termux-native binaries only.

### B. Official Android SDK/NDK through compatible local Linux environment
- Compatibility on this tablet: **NO** (official NDK host binaries are not Termux-aarch64 native here). Would require a separate Linux host (x86_64 or supported) or proot/chroot with compatible binaries (not set up/verified).
- Can produce genuine Android APK: **YES on compatible host**.
- Requirements: Android SDK cmdline-tools, NDK r27+, JDK 17, Gradle/AGP, CMake/Ninja, network, several GB disk.

### C. Hosted x86-64 Linux CI runner (official SDK/NDK)
- Compatibility: **YES** (GitHub Actions ubuntu-24.04 supports official Android SDK/NDK actions).
- Installation on tablet: none (runs remotely).
- Storage/network: local only source push; CI downloads toolchains.
- Can produce genuine Android APK/AAB and/or NDK-built .so: **YES**.
- User control from tablet: YES for editing; but push/dispatch requires repo hosting credentials.

### D. Other legitimate build environment
- A local x86_64 Linux PC or WSL2 with official SDK/NDK would work. Not present/verified here.

## Selected pipeline (VERIFIED as prepared, NOT EXECUTED)
**Option C prepared as reproducible workflow**, because it is the only practical official-NDK path available from this environment.

Prepared files (no remote upload performed):
- `.github/workflows/android-arm64.yml` (official android-actions/setup-android + NDK install + SDL3 Android build + Open-rFactor arm64-v8a shared library build + readelf verification + artifact upload)
- `platforms/android-ndk/CMakeLists.txt` (NDK/Android toolchain CMake project; uses SDL3 CONFIG package and Android NDK zlib/log)

## Critical approval/safety note
- This repository is **not a git repo**. I did **not** initialize git, create commits, add remotes, or upload anything.
- The workflow file is local only. Running it requires user-approved git init/remote push/credentials setup (not done).

## Status
- Official SDK: missing locally
- Official NDK: missing locally
- Pipeline prepared: yes (local files only)
- Pipeline executed: no

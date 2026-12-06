# TASK_006_WORKFLOW_VALIDATION

## Scope
Local static validation only. **GitHub Actions workflow was NOT executed.** No remote build results exist.

## Files inspected
- `.github/workflows/android-arm64.yml`
- `platforms/android-ndk/CMakeLists.txt`
- `platforms/android/src/platform/` (`plat_android*.c/h`, compat headers present)
- `platforms/android/src/gfx/gfx_android_stub.c`
- `platforms/pc/src/gfx/{gfx_pc.c,gfx_null.c,gfx_pc.h}`
- `cmake/{sources.cmake,lua.cmake,build_id.cmake}`
- `TASK_005_*` reports

## YAML / workflow checks (VERIFIED locally)
- PyYAML not installed in Termux, so full YAML parser validation unavailable.
- Basic structural check (scripted): required keys/paths present, no tabs, 82 lines => `ISSUES=none`.
- Manual inspection: valid GitHub Actions structure (`name/on/jobs/steps/uses/run/with/env`).

## Corrections made (isolated, verified)
Updated `.github/workflows/android-arm64.yml`:
1. Added push-path triggers for `platforms/android-ndk/**` and `platforms/android-lib/**` (workflow previously missed ndk CMake changes).
2. Added `echo "ANDROID_NDK_HOME=$ANDROID_HOME/ndk/${NDK_VERSION}" >> "$GITHUB_ENV"` after `sdkmanager` install (defensive; avoids relying on implicit env propagation).
3. Added `sudo apt-get install -y ninja-build` (build step uses `cmake -G Ninja`).

No other workflow logic changed.

## Path/reference validation (VERIFIED)
- Workflow builds from `platforms/android-ndk` which exists and contains `CMakeLists.txt`.
- CMake references existing files:
  - `${RFPC_REPO_DIR}/cmake/lua.cmake` OK
  - `${RFPC_REPO_DIR}/cmake/sources.cmake` OK
  - `${RFPC_REPO_DIR}/cmake/build_id.cmake` OK
  - Android platform sources under `platforms/android/src/platform/` OK
  - Android gfx stub `platforms/android/src/gfx/gfx_android_stub.c` OK
  - Reused PC gfx `platforms/pc/src/gfx/gfx_pc.c`, `gfx_null.c` OK
- Artifact path matches CMake output: `CMAKE_LIBRARY_OUTPUT_DIRECTORY` = `dist/android-ndk` and output name `libOpen-rFactor.so` => `dist/android-ndk/libOpen-rFactor.so`.
- Upload artifact path matches: `dist/android-ndk/libOpen-rFactor.so`.

## Toolchain/config validation (STATIC)
- `runs-on: ubuntu-24.04` OK.
- `actions/checkout@v4`, `actions/setup-java@v4` (Temurin 17), `android-actions/setup-android@v3`, `actions/upload-artifact@v4` are current major tags (not pinned to SHA; acceptable but less reproducible).
- SDK/NDK packages pinned by version strings: `ndk;27.2.12479018`, `platforms;android-34`, `build-tools;34.0.0`, `cmake;3.22.1`.
- ABI/API: `ANDROID_ABI=arm64-v8a`, `ANDROID_PLATFORM=android-24`.
- SDL3: downloads official `SDL3-3.2.8.tar.gz` from libsdl-org release tag and builds with official Android NDK toolchain (`-DSDL_SHARED=ON -DSDL_STATIC=OFF`).

## Known limitations (NOT ERRORS, but important)
- Workflow builds **shared library only** (`libOpen-rFactor.so`), not an APK.
- JDK 17 is installed but not used by current .so-only workflow.
- No Android app project/Gradle/Manifest/SDLActivity integration.
- No signing, no APK packaging, no device install test.
- No checksum pinning for SDL3 tarball/action SHAs (supply-chain hardening opportunity).
- `readelf --dyn-syms ... | grep " main" || true` will not fail when `main` missing (intentional? should be tightened when APK entrypoint is defined).

## Result
- Local static validation: **PASS (with limitations)**
- Actual GitHub Actions run: **NOT RUN**
- Official NDK-built artifact produced: **NO**

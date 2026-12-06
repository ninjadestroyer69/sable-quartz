# TASK_003_BLOCKERS

1. **APK toolchain missing (BLOCKING APK)**
   - No Android SDK, Google NDK, JDK, Gradle, aapt2/apksigner/zipalign/adb found.
   - Evidence: command checks returned missing.

2. **Android app integration missing (BLOCKING APK)**
   - No AndroidManifest/Gradle project/SDLActivity/NativeActivity glue in repo.
   - Current output is Termux ELF, not installable APK.

3. **Runtime boot not confirmed (BLOCKING playable milestone)**
   - Native ELF links, but smoke run under `SDL_VIDEODRIVER=dummy` produced only early init lines and no `log.txt` in run dir before timeout.
   - Needs debugger/log instrumentation and proper display backend (Termux-X11 / Android app).

4. **Platform layer is stubbed in critical areas (HIGH RISK)**
   - 124/124 plat symbols present at name-level, but FFB/joy hotplug/gateway/TTF/advanced input/window lifecycle are minimal stubs.
   - Filesystem case/path semantics and rFactor data discovery require validation.

5. **Vulkan/mobile renderer not started (BLOCKING graphics)**
   - Milestone used null renderer + gfx_pc glue; no Android Vulkan surface/lifecycle implementation.

6. **Game data integration unverified (RUNTIME RISK)**
   - `CHTProject-2025` exists and contains `UIData/UI.osc` and `Config.ini`, but engine did not reach confirmed data-load stage in smoke test.

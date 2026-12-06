# TASK_004_RUNTIME_REPORT

## Artifacts
- Preserved Termux ELF (not overwritten): `dist/rfandroid-Debug/Open-rFactor` (23M, built Task 003)
- New shared library: `dist/android-lib/libOpen-rFactor.so` (23M, ELF64 AArch64 shared object)

## Runtime tests
- Android APK install/launch: **NOT RUN** (no APK)
- Android logcat runtime capture: **NOT RUN**
- Native library loaded by Android app: **NOT RUN**
- Engine entry point via Android app lifecycle: **NOT RUN**

## Prior smoke evidence (EXPERIMENTAL, Termux ELF only)
Command:
```bash
timeout 8 env SDL_VIDEODRIVER=dummy RF_GAME_ROOT="$HOME/storage/downloads/CHTProject-2025" RF_RUN_DIR="$HOME/.openrfactor/run" ./dist/rfandroid-Debug/Open-rFactor
```
Observed output:
- `rfandroid: game_root=/data/data/com.termux/files/home/storage/downloads/CHTProject-2025`
- `rfandroid: run_root=/data/data/com.termux/files/home/.openrfactor/run`
- `rfpc: options (off by default but ControllerHotPlug, docs/PORTING_PC.md): ExclusiveFullscreen 0, Tearing 0, NoFocusPause 0, ControllerHotPlug 1, FovBelow34 0, FullColorUI 0, UseConfigVideoMode 0, FFBRecord 0`
- No `~/.openrfactor/run/log.txt` created before timeout.

## Status
- Application launches: **NO (no APK)**
- Native library loads: **NOT RUN**
- Engine initializes: **NOT CONFIRMED**
- Game data loaded: **NOT CONFIRMED** (path exists/read-only; load not confirmed)
- Track loaded: **NO**
- Car drivable: **NO**

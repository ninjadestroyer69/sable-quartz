# TASK_006_UPLOAD_INVENTORY

## Purpose
Proposed **allowlist** for a future Git upload (source/config/docs only). No upload performed.

## Proposed include (source/build config/docs)
- `.github/workflows/android-arm64.yml`
- `cmake/` (build scripts)
- `game/` (shared engine source; 13.45 MB)
- `platforms/` (pc + android + android-lib + android-ndk; 1.43 MB)
- `tools/` (project tools; 0.83 MB)
- `scripts/` (small helper scripts)
- `docs/` (project docs/specs; 9.22 MB)
- Root metadata/docs: `README.md`, `LICENSE`, `NOTICE`, `SECURITY.md`, `THIRD_PARTY_NOTICES.md`, `VERSION`
- Task reports (`TASK_00*_*.md`) **optional** (small; useful for traceability)

## Estimated upload size (allowlist subset)
- Files: **570**
- Total: **26,330,021 bytes (~25.11 MB)** (measured locally)

Top components (MB): game 13.45, docs 9.22, platforms 1.43, tools 0.83, cmake 0.05, root docs/licenses small.

## Explicitly NOT included (see exclusions file)
- `build/` (83M), `dist/` (46M), `packs/` (63M), `themes/` (2.5M unless explicitly approved)
- Any game data (`CHTProject-2025`, GameData/UserData/mods/assets), backups, secrets, keys

## Notes
- `platforms/android/pre_task003_*` backup folder exists inside repo; exclude from upload.
- `.gitignore.proposed` is local-only proposal; can be included after review.
- No binaries required for source build should be uploaded unless CI needs them (currently none).

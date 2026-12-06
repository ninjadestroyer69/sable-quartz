# TASK_006_EXCLUDED_FILES

## Must exclude (private/proprietary/user data)
- `~/storage/downloads/CHTProject-2025/` and any copies (original game data/assets; user-owned, read-only)
- Any `GameData/`, `UserData/`, mods, tracks, cars, textures, sounds, replays, profiles
- Any credentials/tokens/passwords/SSH keys/API keys
- Signing keys/certs: `*.keystore`, `*.jks`, `*.pem`, `*.p12`, `*.key` (except source code .key formats if any; review before upload)

## Must exclude (large/local/generated)
- `build/` (83M) - local build outputs/cache
- `dist/` (46M) - local binaries/artifacts (includes ELF/.so)
- `packs/` (63M) - large packaged assets/binaries; not needed for source build
- `themes/` (2.5M) - review before upload; exclude by default unless confirmed source-only and needed
- `platforms/android/pre_task003_20261206-080410/` and any `*.pre_task*` backups
- logs, temp files, `.cxx/`, `.gradle/`, local.properties

## Exclude by default (sensitive/local config)
- `.env`, `.env.*`, local IDE configs with secrets
- any file containing tokens/credentials
- `local.properties` (Android SDK paths)

## Reason
Prevents leaking private game data, credentials/signing material, and avoids bloating the repo with generated binaries/caches.
